/**
 ******************************************************************************
 * @file    test_code_sync.c
 * @author  dao-code
 * @version 0.1.0
 * @brief   L2/L3 实测：双进程双向 mTLS 同步（3 组场景）、HTTP 壳、并发写与 SLUB 0 泄漏。
 ******************************************************************************
 */

#include "dc_internal.h"

#include <dm.h>
#include <dm/fs_util.h>
#include <dm/mem.h>

#include <stdio.h>  /* printf / fprintf / snprintf */
#include <stdlib.h> /* strtol */
#include <string.h> /* strcmp / strstr / strlen / memcpy / memset */
#ifndef _WIN32
#include <signal.h> /* signal / SIGPIPE / SIG_IGN */
#endif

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

static bool_t dc__make_tmp(dm_in const char *pcTag, dm_out dc_sb_st *pstOut)
{
  dc_sb_st stBase;
  uint8 auRand[4];

  dc_sb_init(&stBase);
  if (DC_ERR_OK != dc_plat_tmpdir(&stBase))
  {
    dc_sb_free(&stBase);
    return DM_FALSE;
  }
  (void)dc_plat_random_bytes(auRand, sizeof(auRand));
  dc_sb_clear(pstOut);
  (void)dc_sb_appendf(pstOut, "%s/%s_%02x%02x%02x%02x", stBase.pcData, pcTag,
                      (unsigned int)auRand[0], (unsigned int)auRand[1], (unsigned int)auRand[2],
                      (unsigned int)auRand[3]);
  dc_sb_free(&stBase);
  return (DM_OK == dm_fs_mkdir_p(pstOut->pcData, 0755)) ? DM_TRUE : DM_FALSE;
}

static uint16 dc__pick_free_port(void)
{
  dm_loop_st stLoop;
  dm_tcp_st stTcp;
  struct sockaddr_in stAddr;
  struct sockaddr_storage stBound;
  int iNameLen = (int)sizeof(stBound);
  uint16 u16Port = 0u;

  if (0 != dm_loop_init(&stLoop))
  {
    return 0u;
  }
  (void)dm_tcp_init(&stLoop, &stTcp);
  (void)dm_ip4_addr("127.0.0.1", 0, &stAddr);
  if (0 == dm_tcp_bind(&stTcp, (const struct sockaddr *)&stAddr, 0u))
  {
    if (0 == dm_tcp_getsockname(&stTcp, (struct sockaddr *)&stBound, &iNameLen))
    {
      u16Port = ntohs(((const struct sockaddr_in *)&stBound)->sin_port);
    }
  }
  dm_close((dm_handle_st *)&stTcp, NULL);
  (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&stLoop);
  return u16Port;
}

static bool_t dc__exec_call(dm_in const char *pcDataDir, dm_in const char *pcActor,
                            dm_in const char *pcAction, dm_in const char *pcArgs,
                            dm_out dc_sb_st *pstOut)
{
  dc_ctx_st *pstCtx = NULL;
  dc_call_req_st stReq;
  dc_error_st stErr;
  dc_err_code_et eRc = DC_ERR_OK;

  dc_err_clear(&stErr);
  eRc = dc_ctx_open(pcDataDir, &pstCtx, &stErr);
  if (DC_ERR_OK != eRc)
  {
    return DM_FALSE;
  }
  memset(&stReq, 0, sizeof(stReq));
  stReq.pstCtx = pstCtx;
  stReq.pcActorId = pcActor;
  stReq.pcAction = pcAction;
  stReq.pcArgsJson = pcArgs;
  eRc = dc_call(&stReq, pstOut, &stErr);
  dc_ctx_free(pstCtx);
  return (DC_ERR_OK == eRc) ? DM_TRUE : DM_FALSE;
}

/* ==========================================================================
 * 1. 子进程服务启停辅助（stdin EOF 优雅退出，零盲等 sleep）
 * ========================================================================== */

typedef struct
{
  dm_loop_st stLoop;
  dm_process_st stProc;
  dm_pipe_st stIn;
  dm_pipe_st stOut;
  dm_timer_st stTimer;
  dc_sb_st stOutBuf;
  int64 i64ExitCode;
  bool_t bReady;
  bool_t bExited;
} dc__child_srv_st;

static void dc__child_alloc(dm_io dm_handle_st *pstH, dm_in size_t uSug, dm_out dm_buf_st *pstBuf)
{
  size_t uSz = (uSug > 1024u) ? 1024u : ((0u == uSug) ? 256u : uSug);
  char *pcP = (char *)dc_mem_alloc(uSz, DC_MEM_TAG_SYNC);

  (void)pstH;
  *pstBuf = dm_buf_init(pcP, (NULL != pcP) ? (unsigned int)uSz : 0u);
  return;
}

static void dc__child_read(dm_io dm_stream_st *pstS, dm_in ssize_t iNread,
                           dm_in const dm_buf_st *pstBuf)
{
  dc__child_srv_st *pstC = (dc__child_srv_st *)pstS->data;

  if ((iNread > 0) && (NULL != pstC) && (NULL != pstBuf->base))
  {
    (void)dc_sb_append_n(&pstC->stOutBuf, pstBuf->base, (size_t)iNread);
    if ((DM_FALSE == pstC->bReady) && (NULL != strstr(pstC->stOutBuf.pcData, "listening on")))
    {
      pstC->bReady = DM_TRUE;
      if (0 == dm_is_closing((dm_handle_st *)&pstC->stTimer))
      {
        (void)dm_timer_stop(&pstC->stTimer);
      }
      dm_stop(&pstC->stLoop);
    }
  }
  dc_mem_free(pstBuf->base);
  if ((iNread < 0) && (0 == dm_is_closing((dm_handle_st *)pstS)))
  {
    dm_close((dm_handle_st *)pstS, NULL);
  }
  return;
}

static void dc__child_timeout(dm_io dm_timer_st *pstT)
{
  dc__child_srv_st *pstC = (dc__child_srv_st *)pstT->data;

  if (NULL != pstC)
  {
    dm_stop(&pstC->stLoop);
  }
  return;
}

static void dc__child_exit(dm_io dm_process_st *pstP, dm_in int64_t i64Status, dm_in int iSig)
{
  dc__child_srv_st *pstC = (dc__child_srv_st *)pstP->data;

  (void)iSig;
  if (NULL != pstC)
  {
    pstC->bExited = DM_TRUE;
    pstC->i64ExitCode = (int64)i64Status;
    if (0 == dm_is_closing((dm_handle_st *)&pstC->stTimer))
    {
      (void)dm_timer_stop(&pstC->stTimer);
    }
    dm_stop(&pstC->stLoop);
  }
  if (0 == dm_is_closing((dm_handle_st *)pstP))
  {
    dm_close((dm_handle_st *)pstP, NULL);
  }
  return;
}

static bool_t dc__child_start(dm_out dc__child_srv_st *pstC, dm_in const char *const *ppcArgv)
{
  dm_process_options_st stOpt;
  dm_stdio_container_st astStdio[3];

  memset(pstC, 0, sizeof(*pstC));
  dc_sb_init(&pstC->stOutBuf);
  if (0 != dm_loop_init(&pstC->stLoop))
  {
    return DM_FALSE;
  }
  (void)dm_pipe_init(&pstC->stLoop, &pstC->stIn, 0);
  (void)dm_pipe_init(&pstC->stLoop, &pstC->stOut, 0);
  (void)dm_timer_init(&pstC->stLoop, &pstC->stTimer);
  pstC->stOut.data = pstC;
  pstC->stTimer.data = pstC;
  pstC->stProc.data = pstC;

  memset(&stOpt, 0, sizeof(stOpt));
  memset(astStdio, 0, sizeof(astStdio));
  astStdio[0].flags = DM_CREATE_PIPE | DM_READABLE_PIPE;
  astStdio[0].data.stream = (dm_stream_st *)&pstC->stIn;
  astStdio[1].flags = DM_CREATE_PIPE | DM_WRITABLE_PIPE;
  astStdio[1].data.stream = (dm_stream_st *)&pstC->stOut;
  astStdio[2].flags = DM_INHERIT_FD;
  astStdio[2].data.fd = 2;

  stOpt.file = ppcArgv[0];
  {
    union
    {
      const char *const *ppcIn;
      char **ppcOut;
    } uArgs;
    uArgs.ppcIn = ppcArgv;
    stOpt.args = uArgs.ppcOut;
  }
  stOpt.stdio_count = 3;
  stOpt.stdio = astStdio;
  stOpt.exit_cb = dc__child_exit;

  if (0 != dm_spawn(&pstC->stLoop, &pstC->stProc, &stOpt))
  {
    dm_close((dm_handle_st *)&pstC->stIn, NULL);
    dm_close((dm_handle_st *)&pstC->stOut, NULL);
    dm_close((dm_handle_st *)&pstC->stTimer, NULL);
    (void)dm_run(&pstC->stLoop, DM_RUN_DEFAULT);
    (void)dm_loop_close(&pstC->stLoop);
    dc_sb_free(&pstC->stOutBuf);
    return DM_FALSE;
  }
  (void)dm_read_start((dm_stream_st *)&pstC->stOut, dc__child_alloc, dc__child_read);
  (void)dm_timer_start(&pstC->stTimer, dc__child_timeout, 5000u, 0u);
  (void)dm_run(&pstC->stLoop, DM_RUN_DEFAULT);
  return pstC->bReady;
}

static int64 dc__child_stop(dm_io dc__child_srv_st *pstC)
{
  if (0 == dm_is_closing((dm_handle_st *)&pstC->stIn))
  {
    dm_close((dm_handle_st *)&pstC->stIn, NULL);
  }
  if (DM_FALSE == pstC->bExited)
  {
    (void)dm_timer_start(&pstC->stTimer, dc__child_timeout, 3000u, 0u);
    (void)dm_run(&pstC->stLoop, DM_RUN_DEFAULT);
  }
  if (0 == dm_is_closing((dm_handle_st *)&pstC->stOut))
  {
    (void)dm_read_stop((dm_stream_st *)&pstC->stOut);
    dm_close((dm_handle_st *)&pstC->stOut, NULL);
  }
  if (0 == dm_is_closing((dm_handle_st *)&pstC->stTimer))
  {
    (void)dm_timer_stop(&pstC->stTimer);
    dm_close((dm_handle_st *)&pstC->stTimer, NULL);
  }
  if (0 == dm_is_closing((dm_handle_st *)&pstC->stProc))
  {
    (void)dm_process_kill(&pstC->stProc, 9);
    dm_close((dm_handle_st *)&pstC->stProc, NULL);
  }
  (void)dm_run(&pstC->stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&pstC->stLoop);
  dc_sb_free(&pstC->stOutBuf);
  return pstC->i64ExitCode;
}

/* ==========================================================================
 * 2. 临时 X.509 双向 mTLS 证书生成（可信 CA + 合法双端 + 双向伪造证书）
 * ========================================================================== */

typedef struct
{
  dc_sb_st stCaPem;
  dc_sb_st stSrvPem;
  dc_sb_st stSrvKey;
  dc_sb_st stCliPem;
  dc_sb_st stCliKey;
  dc_sb_st stRogueCliPem;
  dc_sb_st stRogueCliKey;
  dc_sb_st stRogueSrvPem;
  dc_sb_st stRogueSrvKey;
} dc__pki_st;

static void dc__pki_init(dm_out dc__pki_st *pstP)
{
  dc_sb_init(&pstP->stCaPem);
  dc_sb_init(&pstP->stSrvPem);
  dc_sb_init(&pstP->stSrvKey);
  dc_sb_init(&pstP->stCliPem);
  dc_sb_init(&pstP->stCliKey);
  dc_sb_init(&pstP->stRogueCliPem);
  dc_sb_init(&pstP->stRogueCliKey);
  dc_sb_init(&pstP->stRogueSrvPem);
  dc_sb_init(&pstP->stRogueSrvKey);
  return;
}

static void dc__pki_free(dm_io dc__pki_st *pstP)
{
  dc_sb_free(&pstP->stCaPem);
  dc_sb_free(&pstP->stSrvPem);
  dc_sb_free(&pstP->stSrvKey);
  dc_sb_free(&pstP->stCliPem);
  dc_sb_free(&pstP->stCliKey);
  dc_sb_free(&pstP->stRogueCliPem);
  dc_sb_free(&pstP->stRogueCliKey);
  dc_sb_free(&pstP->stRogueSrvPem);
  dc_sb_free(&pstP->stRogueSrvKey);
  return;
}

static bool_t dc__gen_pki(dm_in const char *pcDir, dm_out dc__pki_st *pstP)
{
  dc_sb_st stScript;
  dc_spawn_res_st stRes;
  bool_t bOk = DM_FALSE;

  dc_sb_init(&stScript);
  (void)dc_sb_appendf(
      &stScript,
      "set -e\n"
      "mkdir -p '%s'\n"
      "cd '%s'\n"
      "cat > ext.cnf <<'EOF'\n"
      "subjectAltName=DNS:localhost,IP:127.0.0.1\n"
      "EOF\n"
      "openssl req -x509 -newkey rsa:2048 -nodes -keyout ca.key -out ca.pem "
      "-days 1 -subj '/CN=dao-code-test-ca' 2>/dev/null\n"
      "openssl req -newkey rsa:2048 -nodes -keyout srv.key -out srv.csr "
      "-subj '/CN=localhost' 2>/dev/null\n"
      "openssl x509 -req -in srv.csr -CA ca.pem -CAkey ca.key -CAcreateserial "
      "-out srv.pem -days 1 -extfile ext.cnf 2>/dev/null\n"
      "openssl req -newkey rsa:2048 -nodes -keyout cli.key -out cli.csr "
      "-subj '/CN=dao-code-client' 2>/dev/null\n"
      "openssl x509 -req -in cli.csr -CA ca.pem -CAkey ca.key -CAcreateserial "
      "-out cli.pem -days 1 2>/dev/null\n"
      "openssl req -x509 -newkey rsa:2048 -nodes -keyout rogue_ca.key -out rogue_ca.pem "
      "-days 1 -subj '/CN=rogue-ca' 2>/dev/null\n"
      "openssl req -newkey rsa:2048 -nodes -keyout rogue_cli.key -out rogue_cli.csr "
      "-subj '/CN=rogue-client' 2>/dev/null\n"
      "openssl x509 -req -in rogue_cli.csr -CA rogue_ca.pem -CAkey rogue_ca.key -CAcreateserial "
      "-out rogue_cli.pem -days 1 2>/dev/null\n"
      "openssl req -newkey rsa:2048 -nodes -keyout rogue_srv.key -out rogue_srv.csr "
      "-subj '/CN=localhost' 2>/dev/null\n"
      "openssl x509 -req -in rogue_srv.csr -CA rogue_ca.pem -CAkey rogue_ca.key -CAcreateserial "
      "-out rogue_srv.pem -days 1 -extfile ext.cnf 2>/dev/null\n",
      pcDir, pcDir);
  if ((DM_OK == dc_plat_spawn_shell_sync(stScript.pcData, NULL, 15000u, &stRes)) &&
      (0 == stRes.i64ExitCode))
  {
    bOk = DM_TRUE;
  }
  dc_spawn_res_free(&stRes);
  dc_sb_free(&stScript);
  if (DM_TRUE == bOk)
  {
    (void)dc_plat_path_join(&pstP->stCaPem, pcDir, "ca.pem");
    (void)dc_plat_path_join(&pstP->stSrvPem, pcDir, "srv.pem");
    (void)dc_plat_path_join(&pstP->stSrvKey, pcDir, "srv.key");
    (void)dc_plat_path_join(&pstP->stCliPem, pcDir, "cli.pem");
    (void)dc_plat_path_join(&pstP->stCliKey, pcDir, "cli.key");
    (void)dc_plat_path_join(&pstP->stRogueCliPem, pcDir, "rogue_cli.pem");
    (void)dc_plat_path_join(&pstP->stRogueCliKey, pcDir, "rogue_cli.key");
    (void)dc_plat_path_join(&pstP->stRogueSrvPem, pcDir, "rogue_srv.pem");
    (void)dc_plat_path_join(&pstP->stRogueSrvKey, pcDir, "rogue_srv.key");
  }
  return bOk;
}

/* ==========================================================================
 * 3. TC-CODE-11: 双进程双向 mTLS 同步（合法双向 + 伪客户端拒连 + 伪服务端拒连）
 * ========================================================================== */

static void dc__seed_offline_peers(dm_in const char *pcSrvDir, dm_in const char *pcCliDir,
                                   dm_in const char *pcRepoDir, dm_out dc_sb_st *pstSnapNameOut,
                                   dm_out char acSnapSha65[65])
{
  dc_sb_st stOut;
  dc_sb_st stArgs;
  dc_sb_st stDocFile;
  dc_json_st *pstDoc = NULL;
  dc_error_st stIgn;

  dc_sb_init(&stOut);
  dc_sb_init(&stArgs);
  dc_sb_init(&stDocFile);
  (void)dm_fs_mkdir_p(pcRepoDir, 0755);
  (void)dc_plat_path_join(&stDocFile, pcRepoDir, "design.md");
  (void)dm_fs_write_atomic(stDocFile.pcData, "# Design v1\nImmutable archive payload\n", 38u, 0644);
  (void)dc_plat_sha256_file_hex(stDocFile.pcData, acSnapSha65);

  /* 服务端离线写：项目 DEMO + S1 + 归档文档 + 问题单 ISS-SRV-1 */
  (void)dc_sb_appendf(&stArgs, "{\"project_code\":\"DEMO\",\"name\":\"Demo\",\"repo_root\":\"%s\"}",
                      pcRepoDir);
  CHECK(DM_TRUE == dc__exec_call(pcSrvDir, "arch", "scope.project_create", stArgs.pcData, &stOut),
        "TC-CODE-11: server created DEMO project");
  CHECK(DM_TRUE == dc__exec_call(pcSrvDir, "arch", "scope.stage_create",
                                 "{\"project_code\":\"DEMO\",\"stage_id\":\"S1\",\"title\":\"S1\"}",
                                 &stOut),
        "TC-CODE-11: server created S1");
  CHECK(DM_TRUE == dc__exec_call(pcSrvDir, "arch", "doc.register",
                                 "{\"project\":\"DEMO\",\"stage_id\":\"S1\",\"doc_id\":\"DOC-1\","
                                 "\"doc_type\":\"LLD\",\"rel_path\":\"design.md\","
                                 "\"title\":\"Design\"}",
                                 &stOut),
        "TC-CODE-11: server registered DOC-1");
  CHECK(DM_TRUE == dc__exec_call(pcSrvDir, "arch", "doc.lifecycle",
                                 "{\"project\":\"DEMO\",\"stage_id\":\"S1\",\"doc_id\":\"DOC-1\","
                                 "\"lifecycle\":\"IN_REVIEW\"}",
                                 &stOut),
        "TC-CODE-11: server DOC-1 IN_REVIEW");
  CHECK(DM_TRUE == dc__exec_call(pcSrvDir, "arch", "doc.lifecycle",
                                 "{\"project\":\"DEMO\",\"stage_id\":\"S1\",\"doc_id\":\"DOC-1\","
                                 "\"lifecycle\":\"APPROVED\"}",
                                 &stOut),
        "TC-CODE-11: server DOC-1 APPROVED");
  CHECK(DM_TRUE == dc__exec_call(pcSrvDir, "arch", "doc.archive",
                                 "{\"project\":\"DEMO\",\"stage_id\":\"S1\",\"doc_id\":\"DOC-1\"}",
                                 &stOut),
        "TC-CODE-11: server archived DOC-1");
  dc_err_clear(&stIgn);
  if (DC_ERR_OK == dc_json_parse(stOut.pcData, stOut.uLen, &pstDoc, &stIgn))
  {
    const char *pcSnap = dc_jget_str(pstDoc, "snap_name");
    if (NULL != pcSnap)
    {
      (void)dc_sb_append(pstSnapNameOut, pcSnap);
    }
    dc_json_free(pstDoc);
  }
  CHECK(pstSnapNameOut->uLen > 0u, "TC-CODE-11: obtained archived snap_name");
  CHECK(DM_TRUE == dc__exec_call(pcSrvDir, "qa", "tracker.create",
                                 "{\"project\":\"DEMO\",\"stage_id\":\"S1\","
                                 "\"issue_key\":\"ISS-SRV-1\",\"title\":\"Server offline bug\","
                                 "\"severity\":\"P1\",\"area\":\"sync\",\"description\":\"d\"}",
                                 &stOut),
        "TC-CODE-11: server created offline ISS-SRV-1");

  /* 客户端离线写：独立建 S2 + 用例 TC-CLI-1 + 问题单 ISS-CLI-1 */
  CHECK(DM_TRUE == dc__exec_call(pcCliDir, "dev", "scope.project_create", stArgs.pcData, &stOut),
        "TC-CODE-11: client created DEMO project offline");
  CHECK(DM_TRUE == dc__exec_call(pcCliDir, "dev", "scope.stage_create",
                                 "{\"project_code\":\"DEMO\",\"stage_id\":\"S1\",\"title\":\"S1\"}",
                                 &stOut),
        "TC-CODE-11: client created S1 offline");
  CHECK(DM_TRUE == dc__exec_call(pcCliDir, "dev", "scope.stage_create",
                                 "{\"project_code\":\"DEMO\",\"stage_id\":\"S2\",\"title\":\"S2\"}",
                                 &stOut),
        "TC-CODE-11: client created S2 offline");
  CHECK(DM_FALSE == dc__exec_call(pcCliDir, "qa", "tc.create",
                                  "{\"project\":\"DEMO\",\"stage_id\":\"S1\","
                                  "\"tc_key\":\"TC-CLI-BAD\",\"title\":\"No Prio\","
                                  "\"preconditions\":\"p\",\"steps\":\"s\",\"expected\":\"e\"}",
                                  &stOut),
        "TC-CODE-11: tc.create rejects missing priority");
  CHECK(DM_TRUE == dc__exec_call(pcCliDir, "qa", "tc.create",
                                 "{\"project\":\"DEMO\",\"stage_id\":\"S1\","
                                 "\"tc_key\":\"TC-CLI-1\",\"title\":\"Client TC\","
                                 "\"priority\":\"P1\",\"preconditions\":\"p\","
                                 "\"steps\":\"s\",\"expected\":\"e\","
                                 "\"test_kind\":\"boundary\",\"req_id\":\"SR-01\"}",
                                 &stOut),
        "TC-CODE-11: client created offline TC-CLI-1");
  CHECK(DM_TRUE == dc__exec_call(pcCliDir, "dev", "tracker.create",
                                 "{\"project\":\"DEMO\",\"stage_id\":\"S1\","
                                 "\"issue_key\":\"ISS-CLI-1\",\"title\":\"Client offline bug\","
                                 "\"severity\":\"P2\",\"area\":\"cli\",\"description\":\"d\"}",
                                 &stOut),
        "TC-CODE-11: client created offline ISS-CLI-1");
  CHECK(DM_TRUE == dc__exec_call(pcCliDir, "arch", "tracker.create",
                                 "{\"project\":\"DEMO\",\"stage_id\":\"S1\","
                                 "\"issue_key\":\"ISS-CLI-CR1\",\"kind\":\"cr\","
                                 "\"title\":\"Client CR\",\"capability_scope\":\"multi-sync\","
                                 "\"compat_impact\":\"N/A\"}",
                                 &stOut),
        "TC-CODE-11: client created offline ISS-CLI-CR1");

  dc_sb_free(&stDocFile);
  dc_sb_free(&stArgs);
  dc_sb_free(&stOut);
  return;
}

static void test_tc11_mtls_sync(dm_in const char *pcBin, dm_in const char *pcTmp)
{
  dc_sb_st stPkiDir;
  dc_sb_st stSrvDir;
  dc_sb_st stCliDir;
  dc_sb_st stRepoDir;
  dc_sb_st stSnapName;
  dc_sb_st stSyncOut;
  dc_sb_st stVerifyOut;
  char acSnapSha[65];
  char acPort[16];
  dc__pki_st stPki;
  dc__child_srv_st stSrv;
  dc_sync_opt_st stOpt;
  dc_error_st stErr;
  uint16 u16Port = dc__pick_free_port();

  dc_sb_init(&stPkiDir);
  dc_sb_init(&stSrvDir);
  dc_sb_init(&stCliDir);
  dc_sb_init(&stRepoDir);
  dc_sb_init(&stSnapName);
  dc_sb_init(&stSyncOut);
  dc_sb_init(&stVerifyOut);
  dc__pki_init(&stPki);
  (void)dc_plat_path_join(&stPkiDir, pcTmp, "pki");
  (void)dc_plat_path_join(&stSrvDir, pcTmp, "srv_data");
  (void)dc_plat_path_join(&stCliDir, pcTmp, "cli_data");
  (void)dc_plat_path_join(&stRepoDir, pcTmp, "demo_repo");

  CHECK(u16Port > 0u, "TC-CODE-11: picked ephemeral port");
  CHECK(DM_TRUE == dc__gen_pki(stPkiDir.pcData, &stPki), "TC-CODE-11: generated temp mTLS PKI");
  dc__seed_offline_peers(stSrvDir.pcData, stCliDir.pcData, stRepoDir.pcData, &stSnapName,
                         acSnapSha);

  /* 1. 启动合法证书 sync-serve 子进程 */
  (void)snprintf(acPort, sizeof(acPort), "%u", (unsigned int)u16Port);
  {
    const char *apcSrv[] = {pcBin,
                            "--data-dir",
                            stSrvDir.pcData,
                            "sync-serve",
                            "--host",
                            "127.0.0.1",
                            "--port",
                            acPort,
                            "--cert",
                            stPki.stSrvPem.pcData,
                            "--key",
                            stPki.stSrvKey.pcData,
                            "--ca",
                            stPki.stCaPem.pcData,
                            "--exit-on-stdin-eof",
                            NULL};
    CHECK(DM_TRUE == dc__child_start(&stSrv, apcSrv),
          "TC-CODE-11 [1/3]: valid mTLS sync-serve child started");
  }

  /* 场景 1: 合法双向 mTLS 证书握手 + 断网双机全量双向增量同步 + 归档拉取 + 幂等与水位线续传 */
  memset(&stOpt, 0, sizeof(stOpt));
  stOpt.pcDataDir = stCliDir.pcData;
  stOpt.pcHost = "127.0.0.1";
  stOpt.u16Port = u16Port;
  stOpt.pcCertPem = stPki.stCliPem.pcData;
  stOpt.pcKeyPem = stPki.stCliKey.pcData;
  stOpt.pcCaPem = stPki.stCaPem.pcData;
  stOpt.pcServerName = "localhost";
  stOpt.u32TimeoutMs = 5000u;

  CHECK(DC_ERR_OK == dc_sync_client_run(&stOpt, &stSyncOut, &stErr),
        "TC-CODE-11 [1/3]: valid mutual mTLS sync #1 succeeded");
  (void)printf("  [mTLS Case 1 #1] %s\n", stSyncOut.pcData);
  CHECK(NULL != strstr(stSyncOut.pcData, "\"blobs_downloaded\":1"),
        "TC-CODE-11 [1/3]: pulled missing archive snapshot blob");

  /* 校验双端数据汇聚 + 归档快照 sha256 + 水位线文件 */
  CHECK(DM_TRUE == dc__exec_call(stCliDir.pcData, "qa", "tracker.list",
                                 "{\"project\":\"DEMO\",\"stage_id\":\"S1\"}", &stVerifyOut),
        "TC-CODE-11: client lists S1 issues");
  CHECK((NULL != strstr(stVerifyOut.pcData, "ISS-SRV-1")) &&
            (NULL != strstr(stVerifyOut.pcData, "ISS-CLI-1")),
        "TC-CODE-11: client has both ISS-SRV-1 and ISS-CLI-1");
  CHECK(DM_TRUE == dc__exec_call(stSrvDir.pcData, "qa", "tracker.list",
                                 "{\"project\":\"DEMO\",\"stage_id\":\"S1\"}", &stVerifyOut),
        "TC-CODE-11: server lists S1 issues");
  CHECK((NULL != strstr(stVerifyOut.pcData, "ISS-SRV-1")) &&
            (NULL != strstr(stVerifyOut.pcData, "ISS-CLI-1")) &&
            (NULL != strstr(stVerifyOut.pcData, "ISS-CLI-CR1")) &&
            (NULL != strstr(stVerifyOut.pcData, "\"compat_impact\":\"N/A\"")),
        "TC-CODE-11: server received client ISS-CLI-1 and ISS-CLI-CR1 intact");
  CHECK(DM_TRUE == dc__exec_call(stSrvDir.pcData, "qa", "tc.get",
                                 "{\"project\":\"DEMO\",\"stage_id\":\"S1\","
                                 "\"tc_key\":\"TC-CLI-1\"}",
                                 &stVerifyOut),
        "TC-CODE-11: server synced TC-CLI-1");
  CHECK((NULL != strstr(stVerifyOut.pcData, "\"test_kind\":\"boundary\"")) &&
            (NULL != strstr(stVerifyOut.pcData, "\"req_id\":\"SR-01\"")),
        "TC-CODE-11: server preserved test_kind & req_id across mTLS sync");
  {
    dc_sb_st stCliSnap;
    dc_sb_st stStatePath;
    char acGotHex[65];
    dc_sb_init(&stCliSnap);
    dc_sb_init(&stStatePath);
    (void)dc_sb_appendf(&stCliSnap, "%s/projects/DEMO/stages/S1/archives/%s", stCliDir.pcData,
                        stSnapName.pcData);
    (void)dc_plat_path_join(&stStatePath, stCliDir.pcData, ".sync_state.json");
    CHECK(DM_TRUE == dc_plat_path_is_file(stCliSnap.pcData),
          "TC-CODE-11: synced archive file exists on client");
    CHECK((DC_ERR_OK == dc_plat_sha256_file_hex(stCliSnap.pcData, acGotHex)) &&
              (0 == strcmp(acGotHex, acSnapSha)),
          "TC-CODE-11: synced archive sha256 matches 64-hex exactly");
    CHECK(DM_TRUE == dc_plat_path_is_file(stStatePath.pcData),
          "TC-CODE-11: client persisted .sync_state.json watermark");
    dc_sb_free(&stStatePath);
    dc_sb_free(&stCliSnap);
  }

  /* 第 2 次重复同步：幂等零新增，全部走 skipped_dup */
  CHECK(DC_ERR_OK == dc_sync_client_run(&stOpt, &stSyncOut, &stErr),
        "TC-CODE-11 [1/3]: idempotent sync #2 succeeded");
  (void)printf("  [mTLS Case 1 #2] %s\n", stSyncOut.pcData);
  CHECK((NULL != strstr(stSyncOut.pcData, "\"pushed_accepted\":0")) &&
            (NULL != strstr(stSyncOut.pcData, "\"pulled_accepted\":0")) &&
            (NULL != strstr(stSyncOut.pcData, "\"blobs_downloaded\":0")),
        "TC-CODE-11 [1/3]: repeat sync is 100% idempotent (0 new)");

  /* 服务端新增 1 单，验证水位线增量续传仅拉取 1 条 */
  CHECK(DM_TRUE == dc__exec_call(stSrvDir.pcData, "qa", "tracker.create",
                                 "{\"project\":\"DEMO\",\"stage_id\":\"S1\","
                                 "\"issue_key\":\"ISS-SRV-2\",\"title\":\"Incremental bug\","
                                 "\"severity\":\"P2\",\"area\":\"sync\",\"description\":\"d\"}",
                                 &stVerifyOut),
        "TC-CODE-11: server appended incremental ISS-SRV-2");
  CHECK(DC_ERR_OK == dc_sync_client_run(&stOpt, &stSyncOut, &stErr),
        "TC-CODE-11 [1/3]: incremental watermark sync #3 succeeded");
  (void)printf("  [mTLS Case 1 #3] %s\n", stSyncOut.pcData);
  CHECK(NULL != strstr(stSyncOut.pcData, "\"pulled_accepted\":1"),
        "TC-CODE-11 [1/3]: watermark resumed and pulled exactly 1 new event");

  /* 场景 2: 客户端持伪造未授信证书被服务端 mTLS 握手拒连 */
  stOpt.pcCertPem = stPki.stRogueCliPem.pcData;
  stOpt.pcKeyPem = stPki.stRogueCliKey.pcData;
  CHECK(DC_ERR_OK != dc_sync_client_run(&stOpt, &stSyncOut, &stErr),
        "TC-CODE-11 [2/3]: rogue client cert rejected by server mTLS handshake");
  (void)printf("  [mTLS Case 2 rogue-client] err[%s]: %s\n", stErr.acCode, stErr.acMessage);

  CHECK(0 == dc__child_stop(&stSrv), "TC-CODE-11: valid sync-serve exited 0 on stdin EOF");

  /* 场景 3: 服务端持伪造未授信证书被客户端 mTLS 握手拒连 */
  u16Port = dc__pick_free_port();
  (void)snprintf(acPort, sizeof(acPort), "%u", (unsigned int)u16Port);
  {
    const char *apcRogueSrv[] = {pcBin,
                                 "--data-dir",
                                 stSrvDir.pcData,
                                 "sync-serve",
                                 "--host",
                                 "127.0.0.1",
                                 "--port",
                                 acPort,
                                 "--cert",
                                 stPki.stRogueSrvPem.pcData,
                                 "--key",
                                 stPki.stRogueSrvKey.pcData,
                                 "--ca",
                                 stPki.stCaPem.pcData,
                                 "--exit-on-stdin-eof",
                                 NULL};
    CHECK(DM_TRUE == dc__child_start(&stSrv, apcRogueSrv),
          "TC-CODE-11 [3/3]: rogue-cert sync-serve child started");
  }
  stOpt.u16Port = u16Port;
  stOpt.pcCertPem = stPki.stCliPem.pcData;
  stOpt.pcKeyPem = stPki.stCliKey.pcData;
  CHECK(DC_ERR_OK != dc_sync_client_run(&stOpt, &stSyncOut, &stErr),
        "TC-CODE-11 [3/3]: rogue server cert rejected by client mTLS handshake");
  (void)printf("  [mTLS Case 3 rogue-server] err[%s]: %s\n", stErr.acCode, stErr.acMessage);
  CHECK(0 == dc__child_stop(&stSrv), "TC-CODE-11: rogue sync-serve exited 0 on stdin EOF");

  dc__pki_free(&stPki);
  dc_sb_free(&stVerifyOut);
  dc_sb_free(&stSyncOut);
  dc_sb_free(&stSnapName);
  dc_sb_free(&stRepoDir);
  dc_sb_free(&stCliDir);
  dc_sb_free(&stSrvDir);
  dc_sb_free(&stPkiDir);
  return;
}

/* ==========================================================================
 * 4. 本地 HTTP 壳全路由与安全鉴权实测（code_http）
 * ========================================================================== */

typedef struct
{
  dm_tcp_st stTcp;
  dm_connect_st stConn;
  dm_write_st stWrite;
  const char *pcReq;
  size_t uReqLen;
  dc_sb_st stResp;
} dc__http_cli_st;

static void dc__hcli_alloc(dm_io dm_handle_st *pstH, dm_in size_t uSug, dm_out dm_buf_st *pstBuf)
{
  size_t uSz = (uSug > 4096u) ? 4096u : ((0u == uSug) ? 1024u : uSug);
  char *pcP = (char *)dc_mem_alloc(uSz, DC_MEM_TAG_HTTP);

  (void)pstH;
  *pstBuf = dm_buf_init(pcP, (NULL != pcP) ? (unsigned int)uSz : 0u);
  return;
}

static void dc__hcli_read(dm_io dm_stream_st *pstS, dm_in ssize_t iNread,
                          dm_in const dm_buf_st *pstBuf)
{
  dc__http_cli_st *pstC = (dc__http_cli_st *)pstS->data;

  if ((iNread > 0) && (NULL != pstC) && (NULL != pstBuf->base))
  {
    (void)dc_sb_append_n(&pstC->stResp, pstBuf->base, (size_t)iNread);
  }
  dc_mem_free(pstBuf->base);
  if ((iNread < 0) && (0 == dm_is_closing((dm_handle_st *)pstS)))
  {
    dm_close((dm_handle_st *)pstS, NULL);
  }
  return;
}

static void dc__hcli_write(dm_io dm_write_st *pstReq, dm_in int iStatus)
{
  dc__http_cli_st *pstC = (dc__http_cli_st *)pstReq->data;

  if ((0 != iStatus) && (0 == dm_is_closing((dm_handle_st *)&pstC->stTcp)))
  {
    dm_close((dm_handle_st *)&pstC->stTcp, NULL);
  }
  return;
}

static void dc__hcli_conn(dm_io dm_connect_st *pstReq, dm_in int iStatus)
{
  dc__http_cli_st *pstC = (dc__http_cli_st *)pstReq->data;
  dm_buf_st stBuf;

  if (0 != iStatus)
  {
    dm_close((dm_handle_st *)&pstC->stTcp, NULL);
    return;
  }
  (void)dm_read_start((dm_stream_st *)&pstC->stTcp, dc__hcli_alloc, dc__hcli_read);
  stBuf = dm_buf_init((char *)pstC->pcReq, (unsigned int)pstC->uReqLen);
  pstC->stWrite.data = pstC;
  (void)dm_write(&pstC->stWrite, (dm_stream_st *)&pstC->stTcp, &stBuf, 1u, dc__hcli_write);
  return;
}

static int dc__http_raw(dm_in uint16 u16Port, dm_in const char *pcReq, dm_out dc_sb_st *pstResp)
{
  dm_loop_st stLoop;
  dc__http_cli_st stCli;
  struct sockaddr_in stAddr;
  int iCode = 0;

  dc_sb_clear(pstResp);
  memset(&stCli, 0, sizeof(stCli));
  stCli.pcReq = pcReq;
  stCli.uReqLen = strlen(pcReq);
  dc_sb_init(&stCli.stResp);
  (void)dm_loop_init(&stLoop);
  (void)dm_tcp_init(&stLoop, &stCli.stTcp);
  stCli.stTcp.data = &stCli;
  stCli.stConn.data = &stCli;
  (void)dm_ip4_addr("127.0.0.1", (int)u16Port, &stAddr);
  (void)dm_tcp_connect(&stCli.stConn, &stCli.stTcp, (const struct sockaddr *)&stAddr,
                       dc__hcli_conn);
  (void)dm_run(&stLoop, DM_RUN_DEFAULT);
  (void)dm_loop_close(&stLoop);
  if ((NULL != stCli.stResp.pcData) && (0 == strncmp(stCli.stResp.pcData, "HTTP/1.1 ", 9u)))
  {
    iCode = (int)strtol(stCli.stResp.pcData + 9u, NULL, 10);
    (void)dc_sb_append_n(pstResp, stCli.stResp.pcData, stCli.stResp.uLen);
  }
  dc_sb_free(&stCli.stResp);
  return iCode;
}

static int dc__http_req(dm_in uint16 u16Port, dm_in const char *pcMethod, dm_in const char *pcPath,
                        dm_in const char *pcTok, dm_in const char *pcBody, dm_out dc_sb_st *pstResp)
{
  dc_sb_st stReq;
  const char *pcB = (NULL != pcBody) ? pcBody : "";
  size_t uBLen = strlen(pcB);
  int iCode = 0;

  dc_sb_init(&stReq);
  (void)dc_sb_appendf(&stReq,
                      "%s %s HTTP/1.1\r\nHost: 127.0.0.1:%u\r\nContent-Type: application/json\r\n"
                      "Content-Length: %zu\r\nConnection: close\r\n",
                      pcMethod, pcPath, (unsigned int)u16Port, uBLen);
  if ((NULL != pcTok) && ('\0' != pcTok[0]))
  {
    (void)dc_sb_appendf(&stReq, "X-Dao-Token: %s\r\n", pcTok);
  }
  (void)dc_sb_append(&stReq, "\r\n");
  if (uBLen > 0u)
  {
    (void)dc_sb_append_n(&stReq, pcB, uBLen);
  }
  iCode = dc__http_raw(u16Port, stReq.pcData, pstResp);
  dc_sb_free(&stReq);
  return iCode;
}

static void test_http_shell(dm_in const char *pcBin, dm_in const char *pcTmp)
{
  dc_sb_st stDataDir;
  dc_sb_st stTokDir;
  dc_sb_st stTokPath;
  dc_sb_st stTok;
  dc_sb_st stResp;
  dc__child_srv_st stSrv;
  dc_error_st stErr;
  char acPort[16];
  uint16 u16Port = dc__pick_free_port();

  dc_sb_init(&stDataDir);
  dc_sb_init(&stTokDir);
  dc_sb_init(&stTokPath);
  dc_sb_init(&stTok);
  dc_sb_init(&stResp);
  (void)dc_plat_path_join(&stDataDir, pcTmp, "http_data");
  (void)dc_plat_path_join(&stTokDir, pcTmp, "http_local");
  (void)dm_fs_mkdir_p(stTokDir.pcData, 0700);
  (void)dm_os_setenv("DAO_LOCAL_DIR", stTokDir.pcData);
  (void)snprintf(acPort, sizeof(acPort), "%u", (unsigned int)u16Port);

  {
    const char *apcServe[] = {pcBin,    "--data-dir", stDataDir.pcData,      "serve",
                              "--port", acPort,       "--exit-on-stdin-eof", NULL};
    CHECK(DM_TRUE == dc__child_start(&stSrv, apcServe), "HTTP: dao-code serve child started");
  }
  (void)dc_http_token_path(u16Port, &stTokPath);
  CHECK(DM_TRUE == dc_plat_path_is_file(stTokPath.pcData), "HTTP: serve-code-<port>.json created");
  CHECK(DC_ERR_OK == dc_http_token_read(u16Port, &stTok, &stErr), "HTTP: token read succeeded");
  CHECK(64u == stTok.uLen, "HTTP: generated 64-hex token");

  /* 鉴权与安全防护（含 W4-02 端口段绕过、非法 Header 名、重复 Content-Length、7段路径越界） */
  CHECK(200 == dc__http_req(u16Port, "GET", "/api/health", NULL, NULL, &stResp),
        "HTTP: GET /api/health exempt from token returns 200");
  CHECK(401 == dc__http_req(u16Port, "GET", "/api/projects", NULL, NULL, &stResp),
        "HTTP: GET /api/projects without token returns 401");
  CHECK(403 ==
            dc__http_raw(u16Port,
                         "GET /api/health HTTP/1.1\r\nHost: evil.com\r\nConnection: close\r\n\r\n",
                         &stResp),
        "HTTP: forged Host returns 403");
  CHECK(403 == dc__http_raw(u16Port,
                            "GET /api/health HTTP/1.1\r\nHost: 127.0.0.1:80@evil.com\r\n"
                            "Connection: close\r\n\r\n",
                            &stResp),
        "W4-02: Host 127.0.0.1:80@evil.com bypass rejected with 403");
  CHECK(403 == dc__http_raw(u16Port,
                            "GET /api/health HTTP/1.1\r\nHost: localhost:99999\r\n"
                            "Connection: close\r\n\r\n",
                            &stResp),
        "W4-02: Host out-of-range port rejected with 403");
  CHECK(403 == dc__http_raw(u16Port,
                            "GET /api/health HTTP/1.1\r\nHost: [::1]:80@evil.com\r\n"
                            "Connection: close\r\n\r\n",
                            &stResp),
        "W4-02: IPv6 Host [::1]:80@evil.com rejected with 403");
  CHECK(403 == dc__http_raw(u16Port,
                            "OPTIONS /api/projects HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                            "Origin: https://evil.example\r\nConnection: close\r\n\r\n",
                            &stResp),
        "HTTP: disallowed Origin returns 403");
  CHECK(403 == dc__http_raw(u16Port,
                            "OPTIONS /api/projects HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                            "Origin: http://127.0.0.1:80@evil.com\r\nConnection: close\r\n\r\n",
                            &stResp),
        "W4-02: Origin port-suffix bypass rejected with 403");
  CHECK(NULL == strstr(stResp.pcData, "Access-Control-Allow-Origin:"),
        "W4-02: rejected Origin never echoed in ACAO header");
  CHECK(400 == dc__http_raw(u16Port,
                            "POST /api/projects HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                            "Content-Length: 2\r\nContent-Length: 2\r\n"
                            "Connection: close\r\n\r\n{}",
                            &stResp),
        "W4-02: duplicate Content-Length rejected with 400");
  CHECK(400 == dc__http_raw(u16Port,
                            "GET /api/health HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                            "Bad Header: 1\r\nConnection: close\r\n\r\n",
                            &stResp),
        "W4-02: invalid RFC 7230 header name rejected with 400");
  CHECK(400 == dc__http_raw(u16Port,
                            "GET /api/health HTTP/1.1\r\nHost: 127.0.0.1\r\n"
                            "Origin: http://127.0.0.1\x01evil\r\nConnection: close\r\n\r\n",
                            &stResp),
        "W4-02: CTL byte in Origin header rejected with 400");
  CHECK(NULL == strstr(stResp.pcData, "Access-Control-Allow-Origin:"),
        "W4-02: CTL Origin never echoed in ACAO header");
  CHECK(404 == dc__http_req(u16Port, "POST", "/api/projects/HTTP1/stages/S1/status/extra",
                            stTok.pcData, "{\"status\":\"LOCKED\"}", &stResp),
        "W4-06: 7-segment path rejected with 404 instead of truncating");

  /* 业务路由 + 409 + 404 + /api/verify */
  CHECK(200 == dc__http_req(u16Port, "POST", "/api/projects", stTok.pcData,
                            "{\"project_code\":\"HTTP1\",\"name\":\"H1\",\"repo_root\":\".\"}",
                            &stResp),
        "HTTP: POST /api/projects returns 200");
  CHECK(200 == dc__http_req(u16Port, "POST", "/api/projects/HTTP1/stages", stTok.pcData,
                            "{\"stage_id\":\"S1\",\"title\":\"Stage 1\"}", &stResp),
        "HTTP: POST /api/projects/HTTP1/stages returns 200");
  CHECK(200 == dc__http_req(u16Port, "POST", "/api/issues", stTok.pcData,
                            "{\"project\":\"HTTP1\",\"stage_id\":\"S1\","
                            "\"issue_key\":\"ISS-H1\",\"title\":\"HTTP bug\","
                            "\"severity\":\"P1\",\"area\":\"http\",\"description\":\"d\"}",
                            &stResp),
        "HTTP: POST /api/issues returns 200");
  CHECK(200 == dc__http_req(u16Port, "GET", "/api/issues?project=HTTP1&stage_id=S1", stTok.pcData,
                            NULL, &stResp),
        "HTTP: GET /api/issues returns 200");
  CHECK(NULL != strstr(stResp.pcData, "ISS-H1"), "HTTP: GET /api/issues contains ISS-H1");
  CHECK(409 == dc__http_req(u16Port, "POST", "/api/issues/ISS-H1/transition", stTok.pcData,
                            "{\"project\":\"HTTP1\",\"stage_id\":\"S1\","
                            "\"action\":\"mark_committed\"}",
                            &stResp),
        "HTTP: illegal OPEN->mark_committed returns 409");
  CHECK(200 == dc__http_req(u16Port, "POST", "/api/verify", stTok.pcData,
                            "{\"commands\":[\"echo http_gate_ok\"]}", &stResp),
        "HTTP: POST /api/verify returns 200");
  CHECK(NULL != strstr(stResp.pcData, "\"pass\":true"), "HTTP: /api/verify pass==true");
  CHECK(404 == dc__http_req(u16Port, "GET", "/api/unknown-route", stTok.pcData, NULL, &stResp),
        "HTTP: unknown route returns 404");

  CHECK(0 == dc__child_stop(&stSrv), "HTTP: serve exited 0 on stdin EOF");
  CHECK(DM_FALSE == dc_plat_path_exists(stTokPath.pcData),
        "HTTP: serve deleted serve-code-<port>.json on exit");

  dc_sb_free(&stResp);
  dc_sb_free(&stTok);
  dc_sb_free(&stTokPath);
  dc_sb_free(&stTokDir);
  dc_sb_free(&stDataDir);
  return;
}

/* ==========================================================================
 * 5. TC-CODE-12: 多线程并发写入 JSONL 零损坏 + SLUB 全 tag 0 泄漏
 * ========================================================================== */

typedef struct
{
  const char *pcDataDir;
  int iWorkerId;
  int iOkCount;
} dc__conc_arg_st;

static void dc__conc_worker(dm_io void *pvArg)
{
  dc__conc_arg_st *pstA = (dc__conc_arg_st *)pvArg;
  dc_sb_st stArgs;
  dc_sb_st stOut;
  int iN = 0;

  dc_sb_init(&stArgs);
  dc_sb_init(&stOut);
  for (iN = 0; iN < 5; iN++)
  {
    dc_sb_clear(&stArgs);
    (void)dc_sb_appendf(&stArgs,
                        "{\"project\":\"CONC\",\"stage_id\":\"S1\","
                        "\"issue_key\":\"ISS-W%d-%d\",\"title\":\"Concurrent %d-%d\","
                        "\"severity\":\"P2\",\"area\":\"core\",\"description\":\"d\"}",
                        pstA->iWorkerId, iN, pstA->iWorkerId, iN);
    if (DM_TRUE == dc__exec_call(pstA->pcDataDir, "dev", "tracker.create", stArgs.pcData, &stOut))
    {
      pstA->iOkCount++;
    }
  }
  dc_sb_free(&stOut);
  dc_sb_free(&stArgs);
  return;
}

static void test_tc12_concurrent_writes(dm_in const char *pcTmp)
{
  dc_sb_st stDir;
  dc_sb_st stOut;
  dm_thread_t astThreads[4];
  dc__conc_arg_st astArgs[4];
  int iIdx = 0;
  int iTotalOk = 0;

  dc_sb_init(&stDir);
  dc_sb_init(&stOut);
  (void)dc_plat_path_join(&stDir, pcTmp, "conc_data");
  CHECK(DM_TRUE == dc__exec_call(stDir.pcData, "arch", "scope.project_create",
                                 "{\"project_code\":\"CONC\",\"name\":\"C\",\"repo_root\":\".\"}",
                                 &stOut),
        "TC-CODE-12: created CONC project");
  CHECK(DM_TRUE == dc__exec_call(stDir.pcData, "arch", "scope.stage_create",
                                 "{\"project_code\":\"CONC\",\"stage_id\":\"S1\",\"title\":\"S1\"}",
                                 &stOut),
        "TC-CODE-12: created CONC/S1");

  for (iIdx = 0; iIdx < 4; iIdx++)
  {
    astArgs[iIdx].pcDataDir = stDir.pcData;
    astArgs[iIdx].iWorkerId = iIdx;
    astArgs[iIdx].iOkCount = 0;
    CHECK(0 == dm_thread_create(&astThreads[iIdx], dc__conc_worker, &astArgs[iIdx]),
          "TC-CODE-12: spawned concurrent writer thread");
  }
  for (iIdx = 0; iIdx < 4; iIdx++)
  {
    (void)dm_thread_join(&astThreads[iIdx]);
    iTotalOk += astArgs[iIdx].iOkCount;
  }
  CHECK(20 == iTotalOk, "TC-CODE-12: all 20 concurrent writes succeeded");
  CHECK(DM_TRUE == dc__exec_call(stDir.pcData, "qa", "tracker.list",
                                 "{\"project\":\"CONC\",\"stage_id\":\"S1\"}", &stOut),
        "TC-CODE-12: tracker.list reads concurrent JSONL with 0 corruption");
  CHECK((NULL != strstr(stOut.pcData, "ISS-W0-0")) && (NULL != strstr(stOut.pcData, "ISS-W3-4")),
        "TC-CODE-12: all concurrent issues present in folded ledger");

  dc_sb_free(&stOut);
  dc_sb_free(&stDir);
  return;
}

static void check_slub_zero_leaks(void)
{
  size_t uTags = dm_mem_tag_count();
  size_t uIdx = 0u;
  uint64 u64Blocks = 0u;
  uint64 u64Bytes = 0u;

  for (uIdx = 0u; uIdx < uTags; uIdx++)
  {
    dm_mem_tag_stat_st stS;
    memset(&stS, 0, sizeof(stS));
    dm_mem_tag_stat((int)uIdx, &stS);
    if ((stS.u64LiveBlocks > 0u) || (stS.u64LiveBytes > 0u))
    {
      (void)fprintf(stderr, "  [LEAK] tag=%zu blocks=%llu bytes=%llu\n", uIdx,
                    (unsigned long long)stS.u64LiveBlocks, (unsigned long long)stS.u64LiveBytes);
    }
    u64Blocks += stS.u64LiveBlocks;
    u64Bytes += stS.u64LiveBytes;
  }
  CHECK(0u == u64Blocks, "TC-CODE-12: DM SLUB u64LiveBlocks == 0 across all tags");
  CHECK(0u == u64Bytes, "TC-CODE-12: DM SLUB u64LiveBytes == 0 across all tags");
  CHECK(0u == dm_mem_bad_free_count(), "TC-CODE-12: dm_mem_bad_free_count() == 0");
  return;
}

int main(void)
{
  char acBin[512];
  dc_sb_st stTmp;

#ifndef _WIN32
  (void)signal(SIGPIPE, SIG_IGN);
#endif
  dc_mem_init();
  if ((DM_OK != dc_plat_getenv("DC_TEST_BIN_PATH", acBin, sizeof(acBin))) || ('\0' == acBin[0]))
  {
    (void)fprintf(stderr, "DC_TEST_BIN_PATH not set\n");
    return 1;
  }
  dc_sb_init(&stTmp);
  CHECK(DM_TRUE == dc__make_tmp("dc_sync_test", &stTmp), "created temp sync test directory");
  if (stTmp.uLen > 0u)
  {
    test_tc11_mtls_sync(acBin, stTmp.pcData);
    test_http_shell(acBin, stTmp.pcData);
    test_tc12_concurrent_writes(stTmp.pcData);
    (void)dm_fs_rm_rf(stTmp.pcData);
  }
  dc_sb_free(&stTmp);
  check_slub_zero_leaks();
  (void)printf("test_code_sync: %d passed, %d failed\n", s_iPass, s_iFail);
  return (0 == s_iFail) ? 0 : 1;
}
